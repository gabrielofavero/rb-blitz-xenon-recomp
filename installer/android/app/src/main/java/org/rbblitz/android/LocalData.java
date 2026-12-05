package org.rbblitz.android;

import static org.rbblitz.android.NativeSetup.setupText;

import android.content.ContentResolver;
import android.net.Uri;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.regex.Pattern;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

final class LocalData {
    private static final String MARKER = "rb-blitz-backup-v1";
    private static final Pattern SAVE = Pattern.compile("[0-9A-F]{16}/5841122D/local_save\\.bin");
    private static final int MIB = 1024 * 1024;
    private static final int MAX_ENTRIES = 32;
    private static final String SETTINGS = "settings.toml";
    private static final String[] LOGS = {
        "Diagnostics/game.log", "Diagnostics/game.1.log", "Diagnostics/session-info.txt",
        "Diagnostics/previous.log", "Diagnostics/previous.1.log",
        "Diagnostics/previous-session-info.txt"
    };

    private LocalData() {}

    private static List<String> savedFiles(Path user) throws IOException {
        List<String> paths = new ArrayList<>();
        if (Files.isRegularFile(user.resolve(SETTINGS))) paths.add(SETTINGS);
        if (!Files.isDirectory(user)) return paths;
        try (Stream<Path> entries = Files.list(user)) {
            for (Path entry : entries.filter(Files::isDirectory).limit(4096).toArray(Path[]::new)) {
                String path = entry.getFileName() + "/5841122D/local_save.bin";
                if (SAVE.matcher(path).matches() && Files.isRegularFile(user.resolve(path))) paths.add(path);
            }
        }
        return paths;
    }

    private static long fileLimit(String path) {
        return path.equals(SETTINGS) ? MIB : 2L * MIB + 48;
    }

    private static void copyLog(InputStream input, OutputStream output) throws IOException {
        byte[] buffer = new byte[64 * 1024];
        int remaining = 2 * MIB;
        while (remaining > 0) {
            int length = input.read(buffer, 0, Math.min(remaining, buffer.length));
            if (length < 0) break;
            output.write(buffer, 0, length);
            remaining -= length;
        }
    }

    static void export(ContentResolver resolver, Uri target, Path user, boolean diagnostics) throws IOException {
        if (!ContentResolver.SCHEME_CONTENT.equals(target.getScheme())) throw new IOException(setupText("choose_export"));
        List<String> paths = diagnostics ? new ArrayList<>(List.of(LOGS)) : savedFiles(user);
        paths.removeIf(path -> !Files.isRegularFile(user.resolve(path)));
        if (paths.isEmpty()) throw new IOException(diagnostics ? setupText("no_diagnostics") : setupText("no_saves"));
        if (paths.size() > MAX_ENTRIES) throw new IOException(setupText("backup_too_many_saves"));
        try (OutputStream document = resolver.openOutputStream(target, "wt")) {
            if (document == null) throw new IOException(setupText("cannot_write_selection"));
            try (ZipOutputStream archive = new ZipOutputStream(document)) {
                if (!diagnostics) {
                    archive.putNextEntry(new ZipEntry(MARKER));
                    archive.closeEntry();
                }
                for (String name : paths) {
                    Path source = user.resolve(name);
                    archive.putNextEntry(new ZipEntry(name));
                    try (InputStream input = Files.newInputStream(source)) {
                        if (diagnostics) copyLog(input, archive);
                        else SetupFiles.copy(input, archive, fileLimit(name), () -> false);
                    }
                    archive.closeEntry();
                }
            }
        }
    }

    private static void readBackup(ContentResolver resolver, Uri selected, Path stage) throws IOException {
        if (!ContentResolver.SCHEME_CONTENT.equals(selected.getScheme())) throw new IOException(setupText("choose_exported_backup"));
        try (InputStream document = resolver.openInputStream(selected)) {
            if (document == null) throw new IOException(setupText("cannot_read_backup"));
            try (ZipInputStream archive = new ZipInputStream(document)) {
                ZipEntry entry = archive.getNextEntry();
                if (entry == null || !entry.getName().equals(MARKER) || archive.read() >= 0) {
                    throw new IOException(setupText("invalid_backup"));
                }
                Set<String> seen = new HashSet<>();
                while ((entry = archive.getNextEntry()) != null) {
                    String name = entry.getName();
                    if (entry.isDirectory() || !(name.equals(SETTINGS) || SAVE.matcher(name).matches()) ||
                            !seen.add(name) || seen.size() > MAX_ENTRIES) {
                        throw new IOException(setupText("backup_invalid_entries"));
                    }
                    Path file = stage.resolve(name);
                    Files.createDirectories(file.getParent());
                    try (OutputStream output = Files.newOutputStream(file)) {
                        if (SetupFiles.copy(archive, output, fileLimit(name), () -> false) == 0) {
                            throw new IOException(setupText("backup_empty_file"));
                        }
                    }
                    if (!name.equals(SETTINGS) && !NativeSetup.validateSave(file.toString())) {
                        throw new IOException(setupText("backup_damaged_save"));
                    }
                }
                if (seen.isEmpty()) throw new IOException(setupText("backup_empty"));
            }
        }
    }

    static void restore(ContentResolver resolver, Uri selected, Path files) throws IOException {
        recover(files);
        Path stage = Files.createDirectory(files.resolve(".backup-stage"));
        try {
            readBackup(resolver, selected, stage);
            Files.move(stage, files.resolve(".backup-pending"), StandardCopyOption.ATOMIC_MOVE);
            recover(files);
        } finally {
            SetupFiles.removeTree(stage);
        }
    }

    static void recover(Path files) throws IOException {
        SetupFiles.removeTree(files.resolve(".backup-stage"));
        Path pending = files.resolve(".backup-pending");
        if (!Files.isDirectory(pending)) return;
        // Reapply a committed restore before starting the game if Android killed setup mid-copy.
        Path user = files.resolve("user");
        for (String name : savedFiles(pending)) {
            Path target = user.resolve(name);
            Files.createDirectories(target.getParent());
            Path next = target.resolveSibling(target.getFileName() + ".restore-stage");
            Files.copy(pending.resolve(name), next, StandardCopyOption.REPLACE_EXISTING);
            Files.move(next, target, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
        }
        SetupFiles.removeTree(pending);
    }
}
