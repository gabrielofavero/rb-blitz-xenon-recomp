package org.rbblitz.android;

import static org.rbblitz.android.NativeSetup.setupText;

import android.content.ContentResolver;
import android.content.res.AssetManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.StatFs;
import android.provider.DocumentsContract;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Comparator;
import java.util.function.BooleanSupplier;
import java.util.function.LongConsumer;
import java.util.stream.Stream;

final class SetupFiles {
    private static final long MIB = 1024L * 1024L;
    private static final long MAX_IMPORT = 768 * MIB;
    private static final int MAX_ENTRIES = 4096;
    private static final int MAX_DEPTH = 40;
    private static final String[] DOCUMENT_COLUMNS = {
        DocumentsContract.Document.COLUMN_DOCUMENT_ID,
        DocumentsContract.Document.COLUMN_DISPLAY_NAME,
        DocumentsContract.Document.COLUMN_MIME_TYPE,
        DocumentsContract.Document.COLUMN_SIZE,
    };

    private SetupFiles() {}

    static boolean isBlank(String value) {
        return value.codePoints().allMatch(Character::isWhitespace);
    }

    static void removeTree(Path root) throws IOException {
        if (!Files.exists(root)) return;
        try (Stream<Path> paths = Files.walk(root)) {
            for (Path path : paths.sorted(Comparator.reverseOrder()).toArray(Path[]::new)) {
                Files.deleteIfExists(path);
            }
        }
    }

    static void checkCanceled(BooleanSupplier canceled) throws IOException {
        if (canceled.getAsBoolean()) throw new IOException(setupText("game_setup_canceled"));
    }

    static long copy(InputStream input, OutputStream output, long limit,
                     BooleanSupplier canceled) throws IOException {
        return copy(input, output, limit, canceled, null);
    }

    static long copy(InputStream input, OutputStream output, long limit,
                     BooleanSupplier canceled, LongConsumer progress) throws IOException {
        byte[] buffer = new byte[128 * 1024];
        long copied = 0;
        while (true) {
            checkCanceled(canceled);
            int length = input.read(buffer);
            if (length < 0) return copied;
            if (length > limit - copied) throw new IOException(setupText("source_too_large"));
            output.write(buffer, 0, length);
            copied += length;
            if (progress != null) progress.accept(copied);
        }
    }

    static Path stageSelection(ContentResolver resolver, Uri uri, Path work, boolean isTree,
                               boolean retail, BooleanSupplier canceled) throws IOException {
        if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) {
            throw new IOException(setupText("choose_in_system_picker"));
        }
        long available = new StatFs(work.toString()).getAvailableBytes();
        long reserve = (retail ? 400 : 80) * MIB;
        if (available <= reserve) throw new IOException(setupText("not_enough_import_space"));
        Stage stage = new Stage(resolver, Math.min(MAX_IMPORT, available - reserve), canceled);
        if (isTree) {
            Path destination = Files.createDirectory(work.resolve("folder"));
            stage.tree(uri, DocumentsContract.getTreeDocumentId(uri), destination, 0);
            return destination;
        }
        Path destination = work.resolve(retail ? "game-package" : "ultimate.zip");
        stage.file(uri, destination, -1);
        return destination;
    }

    static void stageSong(ContentResolver resolver, Uri uri, Path work, boolean folder,
                          BooleanSupplier canceled) throws IOException {
        if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme())) {
            throw new IOException(setupText("choose_in_system_picker"));
        }
        long available = new StatFs(work.toString()).getAvailableBytes();
        long remaining = Math.min(MAX_IMPORT, available - 80 * MIB);
        if (remaining <= 0) throw new IOException(setupText("not_enough_import_space"));
        Stage stage = new Stage(resolver, remaining, canceled);
        String treeId = folder ? DocumentsContract.getTreeDocumentId(uri) : null;
        Uri document = folder ? DocumentsContract.buildDocumentUriUsingTree(uri, treeId) : uri;
        try (Cursor cursor = resolver.query(document, DOCUMENT_COLUMNS, null, null, null)) {
            if (cursor == null || !cursor.moveToFirst()) throw new IOException(setupText("cannot_read_selection"));
            Path destination = work.resolve(validName(cursor.getString(1)));
            if (folder) stage.tree(uri, treeId, Files.createDirectory(destination), 0);
            else stage.file(uri, destination, cursor.isNull(3) ? -1 : cursor.getLong(3));
        }
    }

    private static final class Stage {
        private final ContentResolver resolver;
        private final BooleanSupplier canceled;
        private long remaining;
        private int entries;

        Stage(ContentResolver resolver, long remaining, BooleanSupplier canceled) {
            this.resolver = resolver;
            this.remaining = remaining;
            this.canceled = canceled;
        }

        void tree(Uri root, String parent, Path destination, int depth) throws IOException {
            if (depth > MAX_DEPTH) throw new IOException(setupText("source_too_deep"));
            Uri list = DocumentsContract.buildChildDocumentsUriUsingTree(root, parent);
            try (Cursor cursor = resolver.query(list, DOCUMENT_COLUMNS, null, null, null)) {
                if (cursor == null) throw new IOException(setupText("cannot_read_folder"));
                while (cursor.moveToNext()) {
                    checkCanceled(canceled);
                    if (++entries > MAX_ENTRIES) throw new IOException(setupText("source_too_many_entries"));
                    String id = cursor.getString(0);
                    Path child = destination.resolve(validName(cursor.getString(1)));
                    if (Files.exists(child)) throw new IOException(setupText("source_duplicate_entries"));
                    if (DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                        tree(root, id, Files.createDirectory(child), depth + 1);
                    } else {
                        long size = cursor.isNull(3) ? -1 : cursor.getLong(3);
                        file(DocumentsContract.buildDocumentUriUsingTree(root, id), child, size);
                    }
                }
            }
        }

        void file(Uri uri, Path destination, long size) throws IOException {
            if (size > remaining) throw new IOException(setupText("not_enough_import_space"));
            try (InputStream input = resolver.openInputStream(uri)) {
                if (input == null) throw new IOException(setupText("source_not_opened"));
                try (OutputStream output = Files.newOutputStream(destination)) {
                    remaining -= copy(input, output, remaining, canceled);
                }
            }
        }
    }

    private static String validName(String name) throws IOException {
        if (name == null || isBlank(name) || name.equals(".") || name.equals("..") ||
                name.indexOf('/') >= 0 || name.indexOf('\\') >= 0 || name.indexOf('\0') >= 0) {
            throw new IOException(setupText("invalid_filename"));
        }
        return name;
    }

    static void prepareAssets(AssetManager assets, String source, Path destination, String revision,
                              BooleanSupplier canceled) throws IOException {
        Path marker = destination.resolve(".apk-version");
        Path stage = destination.resolveSibling(destination.getFileName() + ".assets-stage");
        Path previous = destination.resolveSibling(destination.getFileName() + ".assets-prev");
        if (!Files.exists(destination) && Files.isDirectory(previous)) {
            Files.move(previous, destination, StandardCopyOption.ATOMIC_MOVE);
        }
        removeTree(stage);
        removeTree(previous);
        if (Files.isRegularFile(marker) && Files.size(marker) <= 32 &&
                revision.equals(new String(Files.readAllBytes(marker), StandardCharsets.UTF_8))) return;

        Files.createDirectory(stage);
        try {
            copyAssets(assets, source, stage, canceled);
            Files.write(stage.resolve(".apk-version"), revision.getBytes(StandardCharsets.UTF_8));
            checkCanceled(canceled);
            if (Files.exists(destination)) {
                Files.move(destination, previous, StandardCopyOption.ATOMIC_MOVE);
            }
            try {
                Files.move(stage, destination, StandardCopyOption.ATOMIC_MOVE);
            } catch (IOException error) {
                if (Files.exists(previous)) Files.move(previous, destination, StandardCopyOption.ATOMIC_MOVE);
                throw error;
            }
            removeTree(previous);
        } finally {
            removeTree(stage);
        }
    }

    private static void copyAssets(AssetManager assets, String source, Path destination,
                                   BooleanSupplier canceled) throws IOException {
        String[] children = assets.list(source);
        if (children == null || children.length == 0) throw new IOException(setupText("resource_missing"));
        for (String child : children) {
            String name = source + '/' + validName(child);
            Path output = destination.resolve(child);
            String[] contents = assets.list(name);
            if (contents != null && contents.length != 0) {
                copyAssets(assets, name, Files.createDirectory(output), canceled);
            } else {
                try (InputStream input = assets.open(name, AssetManager.ACCESS_STREAMING);
                     OutputStream file = Files.newOutputStream(output)) {
                    copy(input, file, Long.MAX_VALUE, canceled);
                }
            }
        }
    }
}
