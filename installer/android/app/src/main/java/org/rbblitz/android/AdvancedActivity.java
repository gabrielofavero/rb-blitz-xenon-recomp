package org.rbblitz.android;

import static org.rbblitz.android.NativeSetup.text;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;
import android.view.View;

import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;

public final class AdvancedActivity extends Activity {
    private static final String DESCRIPTION = "recomp.setup.advanced_description";
    private static final String MESSAGE_STATE = "advanced_message";

    private enum SettingsRequest {
        RESTORE_DEFAULTS("default", "recomp.xbox.app_mode.restore_default"),
        ENABLE_PERFORMANCE_PLUS("performance_plus", "recomp.setup.enable_performance_plus");

        final String token;
        final String label;

        SettingsRequest(String token, String label) {
            this.token = token;
            this.label = label;
        }
    }

    private StartupPanel panel;
    private SettingsRequest confirmation;
    private String messageKey = DESCRIPTION;

    @Override
    protected void onCreate(Bundle savedState) {
        super.onCreate(savedState);
        NativeSetup.setLocale(getResources().getConfiguration().getLocales().get(0).toLanguageTag());
        panel = new StartupPanel(this);
        panel.heading.setText(text("recomp.xbox.app_mode.advanced"));
        panel.detail.setVisibility(View.GONE);
        panel.progress.setVisibility(View.GONE);
        setContentView(panel.root);
        showOptions(savedState == null ? DESCRIPTION : savedState.getString(MESSAGE_STATE, DESCRIPTION));
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        state.putString(MESSAGE_STATE, messageKey);
        super.onSaveInstanceState(state);
    }

    private void showOptions(String message) {
        confirmation = null;
        messageKey = message;
        panel.message.setText(text(message));
        panel.clearActions();
        panel.addAction(text(SettingsRequest.RESTORE_DEFAULTS.label),
                        () -> confirm(SettingsRequest.RESTORE_DEFAULTS));
        panel.addAction(text(SettingsRequest.ENABLE_PERFORMANCE_PLUS.label),
                        () -> confirm(SettingsRequest.ENABLE_PERFORMANCE_PLUS));
        panel.addAction(text(BlitzActivity.running ? "recomp.setup.done" : "recomp.setup.continue"),
                        this::openGameTask);
    }

    private void confirm(SettingsRequest action) {
        confirmation = action;
        panel.message.setText(text(action == SettingsRequest.RESTORE_DEFAULTS
            ? "recomp.xbox.app_mode.confirm" : "recomp.setup.confirm_performance_plus"));
        panel.clearActions();
        panel.addAction(text("recomp.setup.cancel"), () -> showOptions(messageKey)).requestFocus();
        panel.addAction(text(action.label), () -> queueRequest(action));
    }

    private void queueRequest(SettingsRequest action) {
        Path request = getFilesDir().toPath().resolve("settings-restore");
        Path staged = request.resolveSibling("settings-restore.new");
        boolean restoreDefaults = action == SettingsRequest.RESTORE_DEFAULTS;
        try {
            try (FileOutputStream stream = new FileOutputStream(staged.toFile())) {
                stream.write((action.token + "\n").getBytes(StandardCharsets.US_ASCII));
                stream.getFD().sync();
            }
            Files.move(staged, request, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            if (restoreDefaults) {
                showOptions(BlitzActivity.running ? "recomp.setup.restore_on_reopen"
                                                  : "recomp.setup.restore_on_start");
            } else {
                showOptions(BlitzActivity.running ? "recomp.setup.performance_plus_on_return"
                                                  : "recomp.setup.performance_plus_on_start");
            }
        } catch (IOException exception) {
            Log.e("BlitzRecovery", "Could not save settings request", exception);
            showOptions(restoreDefaults ? "recomp.xbox.app_mode.restore_failed"
                                        : "recomp.setup.performance_plus_failed");
        }
    }

    private void openGameTask() {
        // The launcher intent can resume the game or setup from the isolated shortcut task.
        Intent launch = new Intent(Intent.ACTION_MAIN, null, this, SetupActivity.class);
        launch.addCategory(Intent.CATEGORY_LAUNCHER);
        launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(launch);
        finish();
    }

    @Override
    public void onBackPressed() {
        if (confirmation != null) showOptions(messageKey);
        else finish();
    }
}
